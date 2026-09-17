import { Component } from 'react';
import PropTypes from 'prop-types';
import { connect } from 'react-redux';

import NProgress from 'nprogress';

import { MODEL, fetchTariffSubscribers, fetchTariffSubscriber, createTariffSubscriber, updateTariffSubscriber } from 'modules/crud/tariff-subscriber';
import { fetchTariffPlans } from 'modules/crud/tariff-plan';
import { clearActionStatus } from 'modules/crud/actions';
import { select, selectActionStatus } from 'modules/crud/selectors';
import * as Notification from 'modules/notification/actions';

import { TariffSubscriber } from 'components';

const defaultFormData = {
  "status": "active"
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
    const { subscriber, plans, dispatch } = this.props

    if (subscriber.needsFetch) {
      dispatch(subscriber.fetch)
    }
    if (plans.needsFetch) {
      dispatch(plans.fetch)
    }
  }

  componentWillReceiveProps(nextProps) {
    const { subscriber, plans, status } = nextProps
    const { dispatch, action, onHide } = this.props

    if (subscriber.needsFetch) {
      dispatch(subscriber.fetch)
    }
    if (plans.needsFetch) {
      dispatch(plans.fetch)
    }

    if (subscriber.data) {
      this.setState({ formData: subscriber.data })
    } else {
      this.setState({ formData: defaultFormData });
    }

    if (status.response) {
      NProgress.configure({ parent: 'body', trickleSpeed: 5 });
      NProgress.done(true);

      const message = action === 'create' ? "New Tariff subscriber created" : `${status.id} Tariff subscriber updated`;

      dispatch(Notification.success({
        title: 'Tariff Subscriber',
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
    const { subscribers, action } = this.props;
    const { imsi } = formData;

    if (action === 'create' && subscribers && subscribers.data &&
      subscribers.data.filter(sub => sub.imsi === imsi).length > 0) {
      errors.imsi.addError(`'${imsi}' is duplicated`);
    }

    return errors;
  }

  handleSubmit = (formData) => {
    const { dispatch, action } = this.props;

    NProgress.configure({ parent: '#nprogress-base-form', trickleSpeed: 5 });
    NProgress.start();

    if (action === 'create') {
      const now = new Date().toISOString();
      dispatch(createTariffSubscriber({}, { ...formData, created_at: now, updated_at: now }));
    } else if (action === 'update') {
      dispatch(updateTariffSubscriber(formData.imsi, {}, { ...formData, updated_at: new Date().toISOString() }));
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
    const { visible, action, status, subscriber, plans, onHide } = this.props

    return (
      <TariffSubscriber.Edit
        visible={visible}
        action={action}
        formData={this.state.formData}
        plans={plans.data || []}
        isLoading={subscriber.isLoading && !status.pending}
        validate={validate}
        onHide={onHide}
        onSubmit={handleSubmit}
        onError={handleError} />
    )
  }
}

Document = connect(
  (state, props) => ({
    subscribers: select(fetchTariffSubscribers(), state.crud),
    subscriber: select(fetchTariffSubscriber(props.imsi), state.crud),
    plans: select(fetchTariffPlans(), state.crud),
    status: selectActionStatus(MODEL, state.crud, props.action)
  })
)(Document);

export default Document;
