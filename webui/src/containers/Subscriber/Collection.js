import { Component } from 'react';
import PropTypes from 'prop-types';
import { connect } from 'react-redux';

import { MODEL, fetchSubscribers, deleteSubscriber } from 'modules/crud/subscriber';
import { fetchTariffSubscribers, deleteTariffSubscriber } from 'modules/crud/tariff-subscriber';
import { fetchTariffBalances, deleteTariffBalance } from 'modules/crud/tariff-balance';
import { clearActionStatus } from 'modules/crud/actions';
import { select, selectActionStatus } from 'modules/crud/selectors';
import * as Notification from 'modules/notification/actions';

import {
  Layout,
  Subscriber,
  Spinner,
  FloatingButton,
  RefreshButton,
  Blank,
  Dimmed,
  Confirm
} from 'components';

import Document from './Document';

class Collection extends Component {
  state = {
    search: '',
    refreshing: false,
    status: 'all',
    document: {
      action: '',
      visible: false,
      dimmed: false
    },
    confirm: {
      visible: false,
      imsi: ''
    },
    view: {
      visible: false,
      disableOnClickOutside: false,
      imsi: ''
    }
  };

  componentWillMount() {
    const { subscribers, tariffSubscribers, tariffBalances, dispatch } = this.props

    if (subscribers.needsFetch) {
      dispatch(subscribers.fetch)
    }
    if (tariffSubscribers.needsFetch) {
      dispatch(tariffSubscribers.fetch)
    }
    if (tariffBalances.needsFetch) {
      dispatch(tariffBalances.fetch)
    }
  }

  componentWillReceiveProps(nextProps) {
    const { subscribers, tariffSubscribers, tariffBalances, status } = nextProps
    const { dispatch } = this.props

    if (this.state.refreshing && !nextProps.subscribers.isLoading) {
      this.setState({ refreshing: false });
    }

    if (subscribers.needsFetch) {
      dispatch(subscribers.fetch)
    }
    if (tariffSubscribers.needsFetch) {
      dispatch(tariffSubscribers.fetch)
    }
    if (tariffBalances.needsFetch) {
      dispatch(tariffBalances.fetch)
    }

    if (status.response) {
      dispatch(Notification.success({
        title: 'Subscriber',
        message: `${status.id} has been deleted`
      }));
      dispatch(clearActionStatus(MODEL, 'delete'));
    } 

    if (status.error) {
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
          label: 'Dismiss'
        }
      }));
      dispatch(clearActionStatus(MODEL, 'delete'));
    }
  }

  handleSearchChange = (e) => {
    this.setState({
      search: e.target.value
    });
  }

  handleStatusChange = (e) => {
    this.setState({ status: e.target.value });
  }

  handleSearchClear = (e) => {
    this.setState({
      search: '',
      status: 'all'
    });
  }

  handleRefresh = () => {
    const { dispatch } = this.props;
    this.setState({ refreshing: true });
    dispatch(fetchSubscribers({ _refresh: Date.now() }));
    dispatch(fetchTariffSubscribers({ _refresh: Date.now() }));
    dispatch(fetchTariffBalances({ _refresh: Date.now() }));
  }

  documentHandler = {
    show: (action, payload) => {
      this.setState({
        document: {
          action,
          visible: true,
          dimmed: true,
          ...payload
        },
        view: {
          ...this.state.view,
          disableOnClickOutside: true
        }
      })
    },
    hide: () => {
      this.setState({
        document: {
          action: '',
          visible: false,
          dimmed: false
        },
        view: {
          ...this.state.view,
          disableOnClickOutside: false
        }
      })
    },
    actions: {
      create: () => {
        this.documentHandler.show('create');
      },
      update: (imsi) => {
        this.documentHandler.show('update', { imsi });
      }
    }
  }

  confirmHandler = {
    show: (imsi) => {
      this.setState({
        confirm: {
          visible: true,
          imsi,
        },
        view: {
          ...this.state.view,
          disableOnClickOutside: true
        }
      })
    },
    hide: () => {
      this.setState({
        confirm: {
          ...this.state.confirm,
          visible: false
        },
        view: {
          ...this.state.view,
          disableOnClickOutside: false
        }
      })
    },
    actions : {
      delete: () => {
        const { dispatch } = this.props

        if (this.state.confirm.visible === true) {
          this.confirmHandler.hide();
          this.documentHandler.hide();
          this.viewHandler.hide();

          dispatch(deleteSubscriber(this.state.confirm.imsi));
          dispatch(deleteTariffSubscriber(this.state.confirm.imsi));
          dispatch(deleteTariffBalance(this.state.confirm.imsi));
        }
      }
    }
  }

  viewHandler = {
    show: (imsi) => {
      this.setState({
        view: {
          imsi,
          visible: true,
          disableOnClickOutside: false
        }
      });
    },
    hide: () => {
      this.setState({
        view: {
          ...this.state.view,
          visible: false
        }
      })
    }
  }


  render() {
    const {
      handleSearchChange,
      handleStatusChange,
      handleSearchClear,
      documentHandler,
      viewHandler,
      confirmHandler
    } = this;

    const {
      search,
      refreshing,
      status: statusFilter,
      document
    } = this.state;

    const {
      subscribers,
      tariffSubscribers,
      tariffBalances,
      status
    } = this.props

    const {
      isLoading,
      data
    } = subscribers;
    const showSpinner = isLoading || refreshing;

    return (
      <Layout.Content>
        {Object.keys(data).length > 0 && <Subscriber.Search
          onChange={handleSearchChange}
          onStatusChange={handleStatusChange}
          value={search}
          status={statusFilter}
          onClear={handleSearchClear} />}
        {!refreshing && <Subscriber.List
          subscribers={data}
          tariffSubscribers={tariffSubscribers.data || []}
          deletedImsi={status.id}
          onView={viewHandler.show}
          onEdit={documentHandler.actions.update}
          onDelete={confirmHandler.show}
          search={search}
          status={statusFilter}
        />}
        {showSpinner && <Spinner md />}
        <Blank
          visible={!showSpinner && !(Object.keys(data).length > 0)}
          title="ADD A SUBSCRIBER"
          body="You have no subscribers... yet!"
          onTitle={documentHandler.actions.create}
          />
        <RefreshButton onClick={this.handleRefresh}/>
        <FloatingButton onClick={documentHandler.actions.create}/>
        <Subscriber.View
          visible={this.state.view.visible}
          subscriber={data.filter(subscriber =>
            subscriber.imsi === this.state.view.imsi)[0]}
          tariffSubscriber={(tariffSubscribers.data || []).filter(s =>
            s.imsi === this.state.view.imsi)[0]}
          tariffBalance={(tariffBalances.data || []).filter(b =>
            b.imsi === this.state.view.imsi)[0]}
          disableOnClickOutside={this.state.view.disableOnClickOutside}
          onEdit={documentHandler.actions.update}
          onDelete={confirmHandler.show}
          onHide={viewHandler.hide}/>
        <Document 
          { ...document }
          onEdit={documentHandler.actions.update}
          onDelete={confirmHandler.show}
          onHide={documentHandler.hide} />
        <Dimmed visible={document.dimmed} />
        <Confirm
          visible={this.state.confirm.visible}
          message="Delete this subscriber?"
          onOutside={confirmHandler.hide}
          buttons={[
            { text: "CANCEL", action: confirmHandler.hide, info:true },
            { text: "DELETE", action: confirmHandler.actions.delete, danger:true }
          ]}/>
      </Layout.Content>
    )
  }
}

Collection = connect(
  (state) => ({
    subscribers: select(fetchSubscribers(), state.crud),
    tariffSubscribers: select(fetchTariffSubscribers(), state.crud),
    tariffBalances: select(fetchTariffBalances(), state.crud),
    status: selectActionStatus(MODEL, state.crud, 'delete')
  })
)(Collection);

export default Collection;