import { Component } from 'react';
import PropTypes from 'prop-types';
import { connect } from 'react-redux';

import NProgress from 'nprogress';

import { MODEL, fetchTariffBalances, fetchTariffBalance, createTariffBalance, updateTariffBalance } from 'modules/crud/tariff-balance';
import { fetchTariffSubscribers } from 'modules/crud/tariff-subscriber';
import { clearActionStatus } from 'modules/crud/actions';
import { select, selectActionStatus } from 'modules/crud/selectors';
import * as Notification from 'modules/notification/actions';

import { TariffBalance } from 'components';

const defaultFormData = {
  "data_total": 10737418240,
  "voice_total": 3600,
  "sms_total": 100
}

class Document extends Component {
  static propTypes = {
    action: PropTypes.string,
    visible: PropTypes.bool,
    onHide: PropTypes.func
  }

  state = {
    formData: defaultFormData
  }

  componentWillMount() {
    const { balance, dispatch } = this.props

    if (balance.needsFetch) {
      dispatch(balance.fetch)
    }
  }

  componentWillReceiveProps(nextProps) {
    const { balance, status } = nextProps
    const { dispatch, action, onHide } = this.props

    if (balance.needsFetch) {
      dispatch(balance.fetch)
    }

    if (balance.data) {
      this.setState({ formData: balance.data })
    } else {
      this.setState({ formData: defaultFormData });
    }

    if (status.response) {
      NProgress.configure({ parent: 'body', trickleSpeed: 5 });
      NProgress.done(true);

      const message = action === 'create' ? "New balance created" : `${status.id} balance updated`;

      dispatch(Notification.success({
        title: 'Tariff Balance',
        message
      }));

      dispatch(clearActionStatus(MODEL, action));
      onHide();
    }

    if (status.error) {
      NProgress.configure({ parent: 'body', trickleSpeed: 5 });
      NProgress.done(true);

      const response = ((status || {}).error || {}).response || {};
      let title = 'Unknown Code';
      let message = 'Unknown Error';
      if (response.data && response.data.name && response.data.message) {
        title = response.data.name;
        message = response.data.message;
      } else {
        title = response.status;
        message = response.statusText;
      }

      dispatch(Notification.error({
        title,
        message,
        autoDismiss: 0,
        action: { label: 'Dismiss', callback: () => onHide() }
      }));
      dispatch(clearActionStatus(MODEL, action));
    }
  }

  validate = (formData, errors) => {
    const { balances, tariffSubscribers, action } = this.props;
    const { imsi } = formData;

    if (action === 'create') {
      const hasBalance = balances && balances.data &&
        balances.data.filter(b => b.imsi === imsi).length > 0;
      if (hasBalance) {
        errors.imsi.addError(`'${imsi}' already has a balance`);
      }

      const isSubscriber = tariffSubscribers && tariffSubscribers.data &&
        tariffSubscribers.data.filter(s => s.imsi === imsi).length > 0;
      if (!isSubscriber) {
        errors.imsi.addError(`'${imsi}' does not exist in Tariff Subscribers`);
      }
    }

    return errors;
  }

  handleSubmit = (formData) => {
    const { dispatch, action } = this.props;

    NProgress.configure({ parent: '#nprogress-base-form', trickleSpeed: 5 });
    NProgress.start();

    // For create, set initial values
    if (action === 'create') {
      const data = {
        imsi: formData.imsi,
        data_total: formData.data_total,
        data_used: 0,
        data_reserved: 0,
        data_available: formData.data_total,
        voice_total: formData.voice_total,
        voice_used: 0,
        voice_reserved: 0,
        voice_available: formData.voice_total,
        sms_total: formData.sms_total,
        sms_used: 0,
        sms_available: formData.sms_total,
        version: 1
      };
      const now = new Date().toISOString();
      dispatch(createTariffBalance({}, { ...data, created_at: now, updated_at: now }));
    } else if (action === 'update') {
      // For update, recalculate available
      const data = { ...formData };
      data.data_available = data.data_total - data.data_used - data.data_reserved;
      data.voice_available = data.voice_total - data.voice_used - data.voice_reserved;
      data.sms_available = data.sms_total - data.sms_used;
      dispatch(updateTariffBalance(formData.imsi, {}, { ...data, updated_at: new Date().toISOString() }));
    } else {
      throw new Error(`Action type '${action}' is invalid.`);
    }
  }

  handleError = errors => {
    const { dispatch } = this.props;
    errors.map(error =>
      dispatch(Notification.error({
        title: 'Validation Error',
        message: error.stack
      }))
    )
  }

  render() {
    const { validate, handleSubmit, handleError } = this;
    const { visible, action, status, balance, balances, tariffSubscribers, onHide } = this.props

    const existingImsis = (balances.data || []).map(b => b.imsi);
    const allSubscriberImsis = (tariffSubscribers.data || []).map(s => s.imsi);
    const availableImsiList = allSubscriberImsis.filter(imsi => existingImsis.indexOf(imsi) === -1);

    return (
      <TariffBalance.Edit
        visible={visible}
        action={action}
        formData={this.state.formData}
        isLoading={balance.isLoading && !status.pending}
        availableImsiList={availableImsiList}
        validate={validate}
        onHide={onHide}
        onSubmit={handleSubmit}
        onError={handleError} />
    )
  }
}

Document = connect(
  (state, props) => ({
    balances: select(fetchTariffBalances(), state.crud),
    balance: select(fetchTariffBalance(props.imsi), state.crud),
    tariffSubscribers: props.tariffSubscribers || select(fetchTariffSubscribers(), state.crud),
    status: selectActionStatus(MODEL, state.crud, props.action)
  })
)(Document);

export default Document;
