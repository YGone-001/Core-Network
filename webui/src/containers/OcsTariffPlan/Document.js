import { Component } from 'react';
import PropTypes from 'prop-types';
import { connect } from 'react-redux';

import NProgress from 'nprogress';

import { MODEL, fetchOcsTariffPlans, fetchOcsTariffPlan, createOcsTariffPlan, updateOcsTariffPlan } from 'modules/crud/ocs-tariff-plan';
import { clearActionStatus } from 'modules/crud/actions';
import { select, selectActionStatus } from 'modules/crud/selectors';
import * as Notification from 'modules/notification/actions';

import { OcsTariffPlan } from 'components';

const defaultFormData = {
  "status": "active",
  "quota_per_grant": 10485760,
  "validity_time": 300,
  "volume_threshold": 8388608,
  "rules": []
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
    const { plan, dispatch } = this.props

    if (plan.needsFetch) {
      dispatch(plan.fetch)
    }
  }

  componentWillReceiveProps(nextProps) {
    const { plan, status } = nextProps
    const { dispatch, action, onHide } = this.props

    if (plan.needsFetch) {
      dispatch(plan.fetch)
    }

    if (plan.data) {
      this.setState({ formData: plan.data })
    } else {
      this.setState({ formData: defaultFormData });
    }

    if (status.response) {
      NProgress.configure({
        parent: 'body',
        trickleSpeed: 5
      });
      NProgress.done(true);

      const message = action === 'create' ? "New tariff plan created" : `${status.id} tariff plan updated`;

      dispatch(Notification.success({
        title: 'OCS Tariff Plan',
        message
      }));

      dispatch(clearActionStatus(MODEL, action));
      onHide();
    }

    if (status.error) {
      NProgress.configure({
        parent: 'body',
        trickleSpeed: 5
      });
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
        action: {
          label: 'Dismiss',
          callback: () => onHide()
        }
      }));
      dispatch(clearActionStatus(MODEL, action));
    }
  }

  validate = (formData, errors) => {
    const { plans, action } = this.props;
    const { plan_id } = formData;

    if (action === 'create' && plans && plans.data &&
      plans.data.filter(plan => plan.plan_id === plan_id).length > 0) {
      errors.plan_id.addError(`'${plan_id}' is duplicated`);
    }

    if (formData.rules) {
      let ruleIds = formData.rules.map(r => r.rule_id);
      let duplicates = {};
      for (let i = 0; i < ruleIds.length; i++) {
        if (duplicates.hasOwnProperty(ruleIds[i])) {
          duplicates[ruleIds[i]].push(i);
        } else if (ruleIds.lastIndexOf(ruleIds[i]) !== i) {
          duplicates[ruleIds[i]] = [i];
        }
      }
      for (let key in duplicates) {
        duplicates[key].forEach(index =>
          errors.rules[index].rule_id.addError(`'${key}' is duplicated`));
      }
    }

    return errors;
  }

  handleSubmit = (formData) => {
    const { dispatch, action } = this.props;

    NProgress.configure({
      parent: '#nprogress-base-form',
      trickleSpeed: 5
    });
    NProgress.start();

    if (action === 'create') {
      dispatch(createOcsTariffPlan({}, formData));
    } else if (action === 'update') {
      dispatch(updateOcsTariffPlan(formData.plan_id, {}, formData));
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
    const {
      validate,
      handleSubmit,
      handleError
    } = this;

    const {
      visible,
      action,
      status,
      plan,
      onHide
    } = this.props

    return (
      <OcsTariffPlan.Edit
        visible={visible}
        action={action}
        formData={this.state.formData}
        isLoading={plan.isLoading && !status.pending}
        validate={validate}
        onHide={onHide}
        onSubmit={handleSubmit}
        onError={handleError} />
    )
  }
}

Document = connect(
  (state, props) => ({
    plans: select(fetchOcsTariffPlans(), state.crud),
    plan: select(fetchOcsTariffPlan(props.planId), state.crud),
    status: selectActionStatus(MODEL, state.crud, props.action)
  })
)(Document);

export default Document;
